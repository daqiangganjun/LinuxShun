#include "StableFile.h"
#include "PosixPath.h"
#include "Unc.h"
#include "Wtf8.h"
#include <sys/file.h>
#include <sys/xattr.h>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStorageInfo>
#include <linux/openat2.h>
#include <sys/stat.h>
#include <sys/syscall.h>

namespace ws::posix {
using namespace Qt::StringLiterals;

QByteArray display(QByteArrayView raw)
{
    // U+E000 后跟两个十六进制数字。它本身的首字节也转义，避免与合法名字冲突。
    constexpr QByteArrayView marker("\xee\x80\x80");
    if (raw.isValidUtf8() && !raw.contains(marker))
        return raw.toByteArray();
    QByteArray out;
    while (!raw.empty()) {
        const auto c = static_cast<unsigned char>(raw.front());
        const auto n = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (raw.size() >= n && raw.first(n).isValidUtf8() && !raw.startsWith(marker)) {
            out += raw.first(n);
            raw.slice(n);
        } else {
            out += marker;
            out += raw.first(1).toByteArray().toHex();
            raw.slice(1);
        }
    }
    return out;
}

void appendName(std::u16string& out, std::string_view raw)
{
    const QByteArrayView bytes(raw);
    if (bytes.isValidUtf8() && !bytes.contains("\xee\x80\x80"))
        wtf8::decodeAppend(out, raw);
    else
        wtf8::decodeAppend(out, std::string_view(display(bytes)));
}

QString text(std::string_view raw)
{
    std::u16string out;
    appendName(out, raw);
    return QString(reinterpret_cast<const QChar*>(out.data()), out.size());
}

QByteArray native(QStringView path)
{
    if (path.contains(QChar::Null) || !path.isValidUtf16())
        return {};
    const auto bytes = path.toUtf8();
    if (!path.contains(u'\ue000'))
        return bytes;
    QByteArray raw;
    for (qsizetype i = 0; i < bytes.size();) {
        if (QByteArrayView(bytes).sliced(i).startsWith("\xee\x80\x80")) {
            if (bytes.size() - i < 5)
                return {};
            raw += QByteArray::fromHex(bytes.mid(i + 3, 2));
            i += 5;
        } else {
            raw += bytes[i++];
        }
    }
    return display(raw) == bytes ? raw : QByteArray{};
}

QByteArray native(std::wstring_view path)
{
    return native(QString::fromWCharArray(path.data(), path.size()));
}

QString fileList(const QStringList& paths)
{
    return u"linuxshun-files-v1:"_s + QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(paths)).toJson(QJsonDocument::Compact));
}

QStringList files(QStringView value)
{
    constexpr QStringView tag = u"linuxshun-files-v1:";
    if (value.startsWith(tag)) {
        QStringList list;
        for (const auto& item : QJsonDocument::fromJson(value.sliced(tag.size()).toUtf8()).array()) {
            if (!item.isString())
                return {};
            list.append(item.toString());
        }
        return list;
    }
    QStringList list;
    for (auto line : value.split(u'\n', Qt::SkipEmptyParts)) {
        if (line.endsWith(u'\r'))
            line.chop(1);
        if (line.size() >= 2 && line.startsWith(u'"') && line.endsWith(u'"'))
            line = line.mid(1, line.size() - 2);
        list.append(line.toString());
    }
    return list;
}

std::wstring_view leaf(std::wstring_view path) { return path.substr(path.rfind(separator(path)) + 1); }
std::wstring join(std::wstring_view parent, std::wstring_view name)
{
    if (parent.starts_with(L"\\\\"))
        return std::wstring(parent).append(1, L'\\').append(name);
    std::wstring result(parent);
    if (!result.ends_with(L'/'))
        result.push_back(L'/');
    return result.append(name);
}

bool under(std::wstring_view path, std::wstring_view root)
{
    if (separator(root) == L'\\') return unc::contains(root, path);
    while (root.size() > 1 && root.back() == L'/')
        root.remove_suffix(1);
    return !root.empty() && path.starts_with(root)
        && (path.size() == root.size() || root == L"/" || path[root.size()] == L'/');
}

bool forbidden(std::wstring_view path)
{
    if (!path.starts_with(L'/') || path.find(L'\0') != path.npos || path.find(L"//") != path.npos
        || path.find(L"/../") != path.npos || path.find(L"/./") != path.npos || path.ends_with(L"/..") || path.ends_with(L"/."))
        return true;
    for (auto root : {L"/proc", L"/sys", L"/dev", L"/run"})
        if (under(path, root))
            return true;
    return false;
}

int openPath(const QByteArray& path, int flags, mode_t mode)
{
    if (path.isEmpty() || path.contains('\0')) {
        errno = EINVAL;
        return -1;
    }
    open_how how{};
    how.flags = flags | O_CLOEXEC | ((flags & O_PATH) ? 0 : O_NONBLOCK);
    how.mode = mode;
    how.resolve = RESOLVE_NO_SYMLINKS;
    return int(syscall(SYS_openat2, AT_FDCWD, path.constData(), &how, sizeof how));
}

int openRegular(const QByteArray& path, int flags, mode_t mode)
{
    int fd = openPath(path, flags, mode);
    if (fd < 0)
        return fd;
    struct stat st {};
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && (!(flags & O_RDWR) || st.st_nlink == 1))
        return fd;
    ::close(fd);
    errno = EINVAL;
    return -1;
}

Read openForLoad(QFile& file)
{
    const auto path = dataPath(file.fileName());
    int fd = openRegular(native(path));
    if (fd >= 0) {
        if (!flock(fd, LOCK_SH | LOCK_NB) && file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
            return Read::Opened;
        ::close(fd);
        return Read::Unknown;
    }
    if (errno != ENOENT)
        return Read::Unknown;
    QString parent = QFileInfo(file).absolutePath();
    for (;;) {
        Fd dir(openPath(native(QFileInfo(parent).canonicalFilePath().isEmpty() ? parent : QFileInfo(parent).canonicalFilePath()), O_PATH | O_DIRECTORY));
        if (dir.fd >= 0) break;
        if (errno != ENOENT || parent == u"/")
            return Read::Unknown;
        parent = QFileInfo(parent).absolutePath();
    }
    const QStorageInfo volume(parent);
    if (!volume.isReady() || (volume.isRoot() && (path.startsWith(u"/media/") || path.startsWith(u"/mnt/") || path.startsWith(u"/run/"))))
        return Read::Unknown;
    return Read::Missing;
}

bool safeTarget(const QString& file)
{
    Fd parent(openPath(native(QFileInfo(file).absolutePath()), O_DIRECTORY | O_PATH));
    if (parent.fd < 0) return false;
    struct stat st {};
    if (::fstatat(parent.fd, native(QFileInfo(file).fileName()), &st, AT_SYMLINK_NOFOLLOW))
        return errno == ENOENT;
    return S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_uid == geteuid();
}

bool allocate(int fd, std::size_t bytes)
{
    if (::fallocate(fd, 0, 0, bytes) == 0)
        return true;
    qWarning("Index preallocation failed (errno %d)", errno);
    return false;
}
}

namespace ws::posix {
constexpr char tag[] = "user.linuxshun.index";
bool claim(int fd) { return !::fsetxattr(fd, tag, "1", 1, 0); }
bool owned(int fd)
{
    struct stat st {};
    char byte;
    return fd >= 0 && !fstat(fd, &st) && st.st_uid == geteuid() && st.st_nlink == 1
        && ::fgetxattr(fd, tag, &byte, 1) == 1 && byte == '1';
}
bool owned(const QString& path)
{
    Fd fd(openRegular(native(path)));
    return owned(fd.fd);
}
}

void ws::posix::normalizeFavorite(QString& path)
{
    if (path.size() < 2 || path[1] != u':' || !path[0].isLetter())
        return;
    path.replace(u'/', u'\\');
    if (path.size() > 3 && path.endsWith(u'\\'))
        path.chop(1);
}

void ws::posix::discardCreated(const QString& path, int fd)
{
    struct stat before {}, current {};
    const auto bytes = native(path);
    if (!::fstat(fd, &before) && !::lstat(bytes, &current) && current.st_dev == before.st_dev && current.st_ino == before.st_ino)
        ::unlink(bytes);
}
